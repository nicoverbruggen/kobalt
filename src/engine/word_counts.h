#pragma once

#include <QString>
#include <QVector>
#include <QtGlobal>

namespace kobalt {
// Source word offsets, with an exclusive end. An unknown range has no count.
struct WordRange
{
    qint64 first = 0, after = -1;

    qint64 count() const { return after < 0 ? -1 : after - first; }

    bool operator!=(const WordRange &other) const
    {
        return first != other.first || after != other.after;
    }
};

struct WordCountChapter
{
    QString position;
    // -1 means the source destination was not reached in the counted text.
    qint64 words = -1, firstWord = -1;
};

struct DocumentWordCounts
{
    qint64 total = -1;
    QVector<WordCountChapter> chapters;
    bool cached = false;
};
} // namespace kobalt
