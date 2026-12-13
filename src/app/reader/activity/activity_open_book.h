#pragma once
#include <QHash>
#include <QPair>
#include <QString>

namespace kobalt {
// What only the open book can add to its page: where each session started and
// ended in the current layout, and the time left at the reader's pace.
struct ActivityOpenBook
{
    QString book;
    // Percent at the start and end of each session, by its start time.
    QHash<qint64, QPair<int, int>> ranges;
    // The book's progress now.
    int percent = -1;
    // -1 without an estimate.
    qint64 remainingMilliseconds = -1;
};
} // namespace kobalt
