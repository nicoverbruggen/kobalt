#pragma once

#include <QPair>
#include <QString>
#include <QVector>

namespace kobalt {
// The parts of `text` that Bold Mode sets in bold: the start of each word, by
// the same rule as book text. Each range is a UTF-16 start and length.
QVector<QPair<int, int>> boldReadingRanges(const QString &text);
} // namespace kobalt
