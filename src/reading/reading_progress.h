#pragma once
#include "model/native_progress.h"
#include "support/page_labels.h"

namespace kobalt {
// Display progress counts the current page as read. An unknown length is 0%.
double pageProgressFraction(int page, int pages);
int pageProgressPercent(int page, int pages);
// The same progress in tenths of a percent, for one-decimal percentages.
int pageProgressTenths(int page, int pages);

// One reconciler belongs to one book opening. A different position needs a choice,
// unless the host recognizes a normalization of the acknowledged position.
// A choice about an older alert cannot accept a later one.
class ProgressReconciler
{
public:
    using Normalization = bool (*)(const ReadingProgress &, const ReadingProgress &);

    explicit ProgressReconciler(ReadingProgress initial, Normalization normalize = nullptr)
        : latest(initial), acknowledged(initial), normalization(normalize)
    {
    }

    void reset(const ReadingProgress &verified) { latest = acknowledged = verified; }

    void observe(const ReadingProgress &incoming);
    void acknowledge(const ReadingProgress &shown);

    bool pending() const { return latest.valid && !(latest == acknowledged); }

    bool mayWrite(const ReadingProgress &current) const
    {
        return !pending() && current == acknowledged;
    }

    const ReadingProgress &candidate() const { return latest; }

    const ReadingProgress &baseline() const { return acknowledged; }

private:
    ReadingProgress latest, acknowledged;
    Normalization normalization;
};
} // namespace kobalt
