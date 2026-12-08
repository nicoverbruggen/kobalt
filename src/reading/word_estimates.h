#pragma once
#include "reading/reading_bridge.h"
#include <cmath>
#include <limits>
#include <utility>

namespace kobalt::wordEstimates {
struct ReadingChapter
{
    qint64 words = -1;
    int page = 0, pages = 0;
    qint64 firstWord = -1;
};

// A contents entry with no destination owns no interval in the source text.
inline bool unresolvedChapter(const ChapterLink &chapter)
{
    return chapter.words == -1 && chapter.position.isEmpty() && chapter.page < 0;
}

inline ReadingChapter readingChapter(const ReadingActivity &activity)
{
    const auto &selection = activity.chapter;
    if (activity.totalWords < 0 || activity.pages <= 0 || activity.page < 0
        || activity.page >= activity.pages)
        return {};
    if (selection.current < -1 || selection.current >= activity.chapters.size()
        || selection.next < -1 || selection.next >= activity.chapters.size())
        return {};
    if (selection.current >= 0 && selection.current < activity.chapters.size()) {
        if (selection.pages <= 0 || selection.page < 1 || selection.page > selection.pages)
            return {};
        const auto &link = activity.chapters[selection.current];
        return { link.words, selection.page, selection.pages, link.firstWord };
    }
    // The source total includes text before the first table-of-contents entry.
    // Keep that text in the estimate even when it has no chapter of its own.
    qint64 words = activity.totalWords;
    for (const auto &chapter : activity.chapters) {
        if (unresolvedChapter(chapter))
            continue;
        if (chapter.words < 0 || chapter.words > words)
            return {};
        words -= chapter.words;
    }
    const int pages = selection.next >= 0 && selection.next < activity.chapters.size()
            ? qMax(1, activity.chapters[selection.next].page)
            : activity.pages;
    return { words, qBound(1, activity.page + 1, pages), pages, 0 };
}

// The current page within its chapter, from 1, and the chapter's pages. The
// page is 0 when the layout is unknown. Unlike readingChapter, it does not
// need word counts.
inline std::pair<int, int> chapterPage(const ReadingActivity &activity)
{
    const auto &selection = activity.chapter;
    if (activity.pages <= 0 || activity.page < 0 || activity.page >= activity.pages)
        return { 0, 0 };
    if (selection.current < -1 || selection.current >= activity.chapters.size()
        || selection.next < -1 || selection.next >= activity.chapters.size())
        return { 0, 0 };
    if (selection.current >= 0) {
        if (selection.pages <= 0 || selection.page < 1 || selection.page > selection.pages)
            return { 0, 0 };
        return { selection.page, selection.pages };
    }
    const int pages = selection.next >= 0 && selection.next < activity.chapters.size()
            ? qMax(1, activity.chapters[selection.next].page)
            : activity.pages;
    return { qBound(1, activity.page + 1, pages), pages };
}

// The part of the current chapter before this page, from 0 to 1, or -1 when
// the layout is unknown. Nickel's reader stores the same value as
// CurrentChapterProgress, and its sync uploads it as the chapter percentage.
inline double chapterProgress(const ReadingActivity &activity)
{
    const auto [page, pages] = chapterPage(activity);
    return page < 1 ? -1 : double(page - 1) / pages;
}

// The part of the current chapter up to the end of this page, from 0 to 1, or
// -1 when the layout is unknown. Nickel's firmware 4 reader stores this, as a
// whole percentage, on the KEPUB chapter's own row: page 5 of 9 is 55.
inline double chapterReadThroughPage(const ReadingActivity &activity)
{
    const auto [page, pages] = chapterPage(activity);
    return page < 1 ? -1 : double(page) / pages;
}

inline int pageWords(const ReadingActivity &activity)
{
    const auto chapter = readingChapter(activity);
    if (chapter.words < 0 || chapter.pages <= 0)
        return 0;
    return int(qMin<qint64>(chapter.words / chapter.pages, std::numeric_limits<int>::max()));
}

// Only the unread part of the current chapter uses chapter progress. All
// later words use the supplied pace, up to the exclusive end of the range.
inline qint64 boundedBookTime(const ReadingActivity &activity, const ReadingChapter &chapter,
                              qint64 chapterTime, double millisecondsPerWord)
{
    const auto range = activity.estimateRange;
    if (chapterTime < 0 || chapter.firstWord < 0 || chapter.words < 0 || chapter.pages <= 0
        || chapter.firstWord > activity.totalWords - chapter.words || range.first < 0
        || range.after < range.first || range.after > activity.totalWords)
        return -1;

    const qint64 end = chapter.firstWord + chapter.words;
    const double unread =
            double(chapter.words) * (chapter.pages - chapter.page + 1) / chapter.pages;
    const double remaining = qMax(
            0.0, double(qMin(end, range.after)) - qMax(double(range.first), double(end) - unread));
    const qint64 later = qMax(qint64(0), range.after - qMax(end, range.first));
    if (later && !(millisecondsPerWord > 0))
        return -1;
    const double time =
            (unread > 0 ? chapterTime * (remaining / unread) : 0) + later * millisecondsPerWord;
    return std::isfinite(time) && time < double(std::numeric_limits<qint64>::max()) ? qRound64(time)
                                                                                    : -1;
}

// Apply a supplied pace to source counts and the current layout. Learning and
// filtering belong to the caller.
inline ReadingEstimates readingEstimates(const ReadingActivity &activity, double secondsPerWord)
{
    ReadingEstimates result;
    const auto current = readingChapter(activity);
    if (current.words < 0 || current.pages <= 0 || !std::isfinite(secondsPerWord)
        || secondsPerWord <= 0)
        return result;
    const auto seconds = [secondsPerWord](qint64 words) -> qint64 {
        const double value = std::ceil(double(words) * secondsPerWord);
        return words >= 0 && std::isfinite(value) && value <= std::numeric_limits<int>::max()
                ? qint64(value)
                : -1;
    };
    const qint64 chapter = seconds(current.words);
    if (chapter < 0)
        return result;
    const double progress = double(current.page - 1) / current.pages;
    const qint64 left = chapter - qint64(std::ceil(double(chapter) * progress));
    result.chapterMilliseconds = left * 1000;
    if (activity.estimateRange.after != std::numeric_limits<qint64>::max()) {
        result.bookMilliseconds = boundedBookTime(activity, current, result.chapterMilliseconds,
                                                  1000 * secondsPerWord);
        return result;
    }
    qint64 book = left;
    for (int i = 0; i < activity.chapters.size(); ++i) {
        const auto &link = activity.chapters[i];
        const bool follows = current.firstWord >= 0 && link.firstWord >= 0
                ? link.firstWord >= current.firstWord
                        && link.firstWord - current.firstWord >= current.words
                : i > activity.chapter.current;
        if (!follows || i == activity.chapter.current || unresolvedChapter(link))
            continue;
        const qint64 remaining = seconds(link.words);
        if (remaining < 0 || remaining > std::numeric_limits<int>::max() - book)
            return result;
        book += remaining;
    }
    result.bookMilliseconds = book * 1000;
    return result;
}

} // namespace kobalt::wordEstimates
