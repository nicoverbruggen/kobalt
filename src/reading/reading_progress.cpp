#include "reading_progress.h"

namespace kobalt {
// Nickel's reader counts the page on screen as read and rounds down: page 1
// of 83 is 1%, page 82 is 98% and the last page is 100%. Kobalt uses the same
// count, so Kobo's library shows the number that Kobalt shows.
double pageProgressFraction(int page, int pages)
{
    if (pages <= 0)
        return 0;
    return double(qBound(0, page, pages - 1) + 1) / pages;
}

int pageProgressPercent(int page, int pages)
{
    if (pages <= 0)
        return 0;
    return int(100 * (qint64(qBound(0, page, pages - 1)) + 1) / pages);
}

int pageProgressTenths(int page, int pages)
{
    if (pages <= 0)
        return 0;
    return int(1000 * (qint64(qBound(0, page, pages - 1)) + 1) / pages);
}

void ProgressReconciler::offerBookmark(const ReadingProgress &reply)
{
    if (!latest.valid || !reply.valid || reply.book != latest.book || reply.location.isEmpty()
        || reply.modified <= latest.modified || reply.modified <= lastBookmark)
        return;
    // A delayed reply must not reopen a choice the reader already answered.
    lastBookmark = reply.modified;
    remote = reply.samePosition(latest) ? ReadingProgress{} : reply;
}

void ProgressReconciler::observe(const ReadingProgress &incoming)
{
    // Callers read the current committed database row, not queued event data.
    // An older timestamp still needs a choice when its position has changed.
    if (!incoming.valid || incoming.book != latest.book || incoming == latest)
        return;
    // A host may recognize a normalized observation of the acknowledged
    // position. This does not weaken exact comparisons before a write.
    const bool duplicate = incoming.samePosition(acknowledged)
            || (normalization && normalization(acknowledged, incoming));
    latest = incoming;
    if (remote.valid && incoming.modified >= remote.modified)
        remote = {};
    if (duplicate)
        acknowledged = incoming;
}

void ProgressReconciler::acknowledge(const ReadingProgress &shown)
{
    if (!shown.valid || shown.book != latest.book)
        return;
    if (remote == shown)
        remote = {};
    if (latest.samePosition(shown))
        acknowledged = latest;
    else if (shown.modified <= latest.modified)
        acknowledged = shown;
}
} // namespace kobalt
