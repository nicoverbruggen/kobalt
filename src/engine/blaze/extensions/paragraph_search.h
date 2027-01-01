// The planner only needs measured advances, legal breaks and natural space widths.
// A boundary lists the ordinary break first, then successively earlier alternatives.
#pragma once

#include <algorithm>
#include <cmath>

namespace blaze_paragraph {
constexpr int maxLines = 64;
constexpr int ranks = 4;
constexpr int splitsPerBoundary = 2;

// The word index counts consumed spaces. A dictionary break ends partway
// through the next word. Its mark occupies space on the preceding line only.
struct LineEnd {
    int word;
    int offset; // Exclusive source end, or -1 for a missing choice.
    int mark;   // Width of the hyphen, or -1 for a whole word.
    bool split() const { return mark >= 0; }
};

struct Spread {
    double sum = 0, squares = 0, peak = 0;
    int count = 0, widest = 0;
    int loose = 0, veryLoose = 0, hyphens = 0, adjacent = 0, singles = 0;
    void add(int extra, int gaps, int natural) {
        // A lone word leaves a ragged edge, with no adjustable gap.
        if (natural <= 0 || !gaps) {
            ++singles;
            return;
        }
        const double ratio = double(extra) / natural;
        loose += extra > natural;
        veryLoose += extra > 2 * natural;
        sum += ratio;
        squares += ratio * ratio;
        peak = std::max(peak, ratio);
        widest = std::max(widest, (extra + gaps - 1) / gaps);
        ++count;
    }
    double variance() const {
        return count ? (squares - sum * sum / count) / count : 0;
    }
};

// Measure stretch relative to the spaces on this line. A word with no gaps
// leaves its unused width at the margin. Charge that width in units of one
// typical space so a word that nearly fills the line is inexpensive.
inline double lineCost(int extra, int natural, double meanGap) {
    const double ratio = (extra < 0 ? -2.0 * extra : extra)
                       / (natural > 0 ? natural : meanGap);
    return ratio * ratio * ratio;
}

// Keep the cheapest paths to a boundary. The source slot and its rank
// resolve exact ties independently of the order in which paths arrive.
struct Candidates {
    int size;
    double cost[ranks];
    unsigned char loose[ranks], veryLoose[ranks];

    void extend(const Candidates &from, int slot, double edge, unsigned char *parent,
                int extra, int natural, const Spread &reference) {
        // Counts can only increase as a path grows. Reject against the
        // fixed reference, never against whichever path happened to arrive first.
        const bool wide = natural > 0 && extra > natural;
        const bool veryWide = natural > 0 && extra > 2 * natural;
        for (int rank = 0; rank < from.size; ++rank) {
            const int wideCount = from.loose[rank] + wide;
            const int veryWideCount = from.veryLoose[rank] + veryWide;
            if (wideCount > reference.loose || veryWideCount > reference.veryLoose)
                continue;
            const double total = from.cost[rank] + edge;
            const int source = slot * ranks + rank;
            int at = size;
            while (at && (total < cost[at - 1]
                       || (total == cost[at - 1] && source < parent[at - 1]))) {
                if (at < ranks) {
                    cost[at] = cost[at - 1];
                    loose[at] = loose[at - 1];
                    veryLoose[at] = veryLoose[at - 1];
                    parent[at] = parent[at - 1];
                }
                --at;
            }
            if (at == ranks)
                break; // Later paths from this slot are no cheaper.
            cost[at] = total;
            loose[at] = wideCount;
            veryLoose[at] = veryWideCount;
            parent[at] = source;
            if (size < ranks)
                ++size;
        }
    }
};

struct BalanceResult {
    bool loose;
    bool extraHyphens;
    double initialVariance;
};

// Work back from the ragged last line. Defer the quality checks until we
// can compare complete layouts. A rejected path need not end the search.
template<int choices, typename Boundary>
bool balance(const int *advance, int length, int first, int rest, const int *spaces,
             double meanGap, Boundary boundary, int lines, int *selected, BalanceResult &result)
{
    auto limit = [&](LineEnd a) { return a.offset ? advance[a.offset - 1] + rest : first; };
    auto visible = [&](LineEnd b) {
        return b.split() ? advance[b.offset - 1] + b.mark : advance[b.offset - 2];
    };
    auto gapsBefore = [](LineEnd b) { return b.word - !b.split(); };
    auto measure = [&](bool proposed) {
        Spread spread;
        auto start = boundary(0, 0);
        for (int line = 0; line + 1 < lines; ++line) {
            const auto stop = boundary(line + 1, proposed ? selected[line] : 0);
            const int n = gapsBefore(stop);
            spread.add(limit(start) - visible(stop), n - start.word,
                       spaces[n] - spaces[start.word]);
            spread.hyphens += stop.split();
            spread.adjacent += start.split() && stop.split();
            start = stop;
        }
        return spread;
    };
    const auto before = measure(false);
    result = {before.loose != 0, false, before.variance()};
    Candidates rows[2][choices];
    unsigned char path[maxLines][choices][ranks];
    int reachable = 1;
    for (int line = lines - 1; line >= 0; --line) {
        auto *current = rows[line & 1];
        const auto *next = rows[(line + 1) & 1];
        int count = 0;
        for (int a = 0; a < choices; ++a) {
            const auto start = boundary(line, a);
            if (start.offset < 0)
                break;
            const int right = limit(start);
            if (line == lines - 1) {
                if (advance[length - 1] > right)
                    break;
                current[a] = {1, {}, {}, {}};
                ++count;
                continue;
            }
            auto &group = current[a];
            group.size = 0;
            for (int b = 0; b < reachable; ++b) {
                const auto stop = boundary(line + 1, b);
                if (stop.offset <= start.offset)
                    break;
                const int extra = right - visible(stop);
                if (extra < 0)
                    continue;
                const int natural = spaces[gapsBefore(stop)] - spaces[start.word];
                group.extend(next[b], b, lineCost(extra, natural, meanGap), path[line][a],
                             extra, natural, before);
            }
            if (group.size)
                count = a + 1;
        }
        if (!count)
            return false;
        reachable = count;
    }

    for (int rank = 0; rank < rows[0][0].size; ++rank) {
        int parent = rank;
        bool changed = false;
        for (int line = 0; line + 1 < lines; ++line) {
            parent = path[line][parent / ranks][parent % ranks];
            selected[line] = parent / ranks;
            changed |= selected[line] != 0;
        }
        if (!changed)
            break; // The remaining paths cannot improve on ordinary wrapping.
        const auto after = measure(true);
        const int saved = std::max(before.loose - after.loose, before.veryLoose - after.veryLoose);
        if (after.widest > before.widest || after.peak > before.peak
            || after.variance() >= before.variance() || after.singles > before.singles
            || after.loose > before.loose || after.veryLoose > before.veryLoose
            || after.adjacent > before.adjacent || after.hyphens > before.hyphens + saved)
            continue;
        result.loose = after.loose != 0;
        result.extraHyphens = after.hyphens > before.hyphens;
        return true;
    }
    std::fill_n(selected, lines - 1, 0);
    return true;
}
} // namespace blaze_paragraph
