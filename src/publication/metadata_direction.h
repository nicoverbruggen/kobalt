#pragma once
#include <QStringList>

namespace kobalt {
// A leading strong character gives Qt 5 and FriBidi the same paragraph
// direction. Leave automatic direction to the first strong character.
// Add marks to display text only. Search and sync use unmodified metadata.
inline QString directedMetadata(const QString &text, const QString &direction)
{
    if (!text.isEmpty() && (direction == "r" || direction == "l"))
        return QChar(direction == "r" ? 0x200f : 0x200e) + text;
    return text;
}

// Each creator has an independent base direction. In a combined byline a
// later name can start with Latin letters but still have a right-to-left
// base. Use embeddings because the oldest Qt reader lacks isolate support.
inline QString directedCreators(QStringList names, const QString &directions)
{
    if (names.size() == 1)
        return directedMetadata(names.first(), directions);
    for (int i = 0; i < names.size(); ++i) {
        const auto direction = directions.mid(i, 1);
        const bool rtl = direction == "r" || (direction != "l" && names.at(i).isRightToLeft());
        names[i] = QChar(rtl ? 0x202b : 0x202a) + names.at(i) + QChar(0x202c);
    }
    return names.join(", ");
}
} // namespace kobalt
