#pragma once

#include <lvstring.h>
#include <QRegularExpression>

namespace kobalt {
// Keep one small table per pattern for the duration of a marker pass.
// Publishers often use the same few class names on thousands of paragraphs.
class PublisherClassMatches
{
public:
    explicit PublisherClassMatches(const QRegularExpression &pattern) : pattern_(pattern) { }

    bool matches(const lString32 &value) const
    {
        return !value.empty()
                && pattern_.match(QString::fromUtf8(UnicodeToUtf8(value).c_str())).hasMatch();
    }

    bool matchesClass(const lString32 &value)
    {
        if (value.empty())
            return false;
        if (value.length() > 128)
            return matches(value);
        // Compare the entire attribute. A collision only evicts a result.
        auto &entry = entries_[calcStringHash(value.c_str()) % capacity];
        if (entry.value != value) {
            entry.value = value;
            entry.result = matches(value);
        }
        return entry.result;
    }

private:
    struct Entry
    {
        lString32 value;
        bool result = false;
    };

    static constexpr unsigned capacity = 16;
    QRegularExpression pattern_;
    Entry entries_[capacity];
};
} // namespace kobalt
